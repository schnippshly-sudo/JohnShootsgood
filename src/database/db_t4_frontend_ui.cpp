#include "db_t4_oat_adapter.h"

#include <Game/T4/T4.h>
#include <gfx_d3d/r_material.h>
#include <gfx_d3d/r_t4_preview.h>
#include <ui/ui_shared.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

namespace
{
    std::vector<std::unique_ptr<MenuList>> s_menuLists;
    std::vector<std::unique_ptr<menuDef_t>> s_menus;
    std::vector<std::unique_ptr<itemDef_s>> s_items;
    std::vector<std::unique_ptr<listBoxDef_s>> s_listBoxes;
    std::vector<std::unique_ptr<editFieldDef_s>> s_editFields;
    std::vector<std::unique_ptr<multiDef_s>> s_multiValues;
    std::unordered_map<const T4::menuDef_t *, menuDef_t *> s_convertedMenus;
    std::unordered_map<std::string, MenuList *> s_convertedLists;
    std::vector<std::unique_ptr<unsigned char[]>> s_expressionEntries;
    std::vector<std::unique_ptr<expressionEntry * []>> s_expressionPointers;

    Material *ConvertMaterial(const T4::Material *source)
    {
        if (!source || !source->info.name)
            return nullptr;
        if (const auto *resolved = DB_T4OatFindFrontendMaterial(source->info.name))
        {
            if (Material *material = R_T4Preview_RegisterUiMaterial(resolved))
                return material;
        }
        return Material_RegisterHandle(source->info.name[0] == ',' ? source->info.name + 1 : source->info.name,
            IMAGE_TRACK_UI);
    }

    void ConvertWindow(const T4::windowDef_t &source, windowDef_t &destination)
    {
        destination.name = source.name;
        destination.rect = { source.rect.x, source.rect.y, source.rect.w, source.rect.h,
            source.rect.horzAlign, source.rect.vertAlign };
        destination.rectClient = { source.rectClient.x, source.rectClient.y, source.rectClient.w,
            source.rectClient.h, source.rectClient.horzAlign, source.rectClient.vertAlign };
        destination.group = source.group;
        destination.style = source.style;
        destination.border = source.border;
        destination.ownerDraw = source.ownerDraw;
        destination.ownerDrawFlags = source.ownerDrawFlags;
        destination.borderSize = source.borderSize;
        destination.staticFlags = static_cast<int>(source.staticFlags);
        destination.dynamicFlags[0] = static_cast<int>(source.dynamicFlags[0]);
        destination.nextTime = source.nextTime;
        std::memcpy(destination.foreColor, source.foreColor, sizeof(destination.foreColor));
        std::memcpy(destination.backColor, source.backColor, sizeof(destination.backColor));
        std::memcpy(destination.borderColor, source.borderColor, sizeof(destination.borderColor));
        std::memcpy(destination.outlineColor, source.outlineColor, sizeof(destination.outlineColor));
        destination.background = ConvertMaterial(source.background);
    }

    void CopyStatement(const T4::statement_s &source, statement_s &destination)
    {
        destination = {};
        if (source.numEntries <= 0 || source.numEntries > 1024 || !source.entries)
            return;
        auto storage = std::make_unique<unsigned char[]>(sizeof(expressionEntry) * source.numEntries);
        auto *entries = reinterpret_cast<expressionEntry *>(storage.get());
        auto pointers = std::make_unique<expressionEntry *[]>(source.numEntries);
        for (int i = 0; i < source.numEntries; ++i)
        {
            if (!source.entries[i])
                return;
            static_assert(sizeof(expressionEntry) == sizeof(T4::expressionEntry));
            std::memcpy(&entries[i], source.entries[i], sizeof(expressionEntry));
            if (entries[i].type == 0)
            {
                const int t4Operator = static_cast<int>(entries[i].data.op);
                // T4's gamehost occupies IW3's isintermission slot, so it
                // cannot be passed through by numeric value.
                if (t4Operator == 0x50)
                    entries[i].data.op = static_cast<operationEnum>(0x7fffffff);
                // T4 places isintermission at 93; IW3's compatible operator
                // is 80. The schema's names and values are the authority for
                // this remap.
                else if (t4Operator == 93)
                    entries[i].data.op = OP_ISINTERMISSION;
                else if (t4Operator == 82)
                    entries[i].data.op = OP_T4_ISSPLITSCREENHOST;
            }
            pointers[i] = &entries[i];
        }
        destination.numEntries = source.numEntries;
        destination.entries = pointers.get();
        s_expressionEntries.push_back(std::move(storage));
        s_expressionPointers.push_back(std::move(pointers));
    }

    listBoxDef_s *ConvertListBox(const T4::listBoxDef_s *source)
    {
        if (!source)
            return nullptr;
        auto result = std::make_unique<listBoxDef_s>();
        result->mousePos = source->mousePos;
        result->startPos[0] = source->startPos[0];
        result->endPos[0] = source->endPos[0];
        result->drawPadding = source->drawPadding;
        result->elementWidth = source->elementWidth;
        result->elementHeight = source->elementHeight;
        result->elementStyle = source->elementStyle;
        result->numColumns = source->numColumns;
        std::memcpy(result->columnInfo, source->columnInfo, sizeof(result->columnInfo));
        result->doubleClick = source->onDoubleClick;
        result->notselectable = source->notselectable;
        result->noScrollBars = source->noScrollBars;
        result->usePaging = source->usePaging;
        std::memcpy(result->selectBorder, source->selectBorder, sizeof(result->selectBorder));
        std::memcpy(result->disableColor, source->disableColor, sizeof(result->disableColor));
        result->selectIcon = ConvertMaterial(source->selectIcon);
        listBoxDef_s *pointer = result.get();
        s_listBoxes.emplace_back(std::move(result));
        return pointer;
    }

    itemDef_s *ConvertItem(const T4::itemDef_s *source, menuDef_t *parent)
    {
        if (!source)
            return nullptr;
        auto result = std::make_unique<itemDef_s>();
        ConvertWindow(source->window, result->window);
        result->textRect[0] = { source->textRect[0].x, source->textRect[0].y,
            source->textRect[0].w, source->textRect[0].h,
            source->textRect[0].horzAlign, source->textRect[0].vertAlign };
        result->type = source->type;
        result->dataType = source->dataType;
        result->alignment = source->alignment;
        result->fontEnum = source->fontEnum;
        result->textAlignMode = source->textAlignMode;
        result->textalignx = source->textalignx;
        result->textaligny = source->textaligny;
        result->textscale = source->textscale;
        result->textStyle = source->textStyle;
        result->gameMsgWindowIndex = source->gameMsgWindowIndex;
        result->gameMsgWindowMode = source->gameMsgWindowMode;
        result->text = source->text;
        result->itemFlags = static_cast<int>(source->itemFlags);
        result->parent = parent;
        result->mouseEnterText = source->mouseEnterText;
        result->mouseExitText = source->mouseExitText;
        result->mouseEnter = source->mouseEnter;
        result->mouseExit = source->mouseExit;
        result->action = source->action;
        result->onAccept = source->onAccept;
        result->onFocus = source->onFocus;
        result->leaveFocus = source->leaveFocus;
        result->dvar = source->dvar;
        result->dvarTest = source->dvarTest;
        result->onKey = reinterpret_cast<ItemKeyHandler *>(source->onKey);
        result->enableDvar = source->enableDvar;
        result->dvarFlags = source->dvarFlags;
        // Adapt the T4 focus alias into a native list before giving it to UI
        // code. The original alias object belongs to the separate T4 Zone.
        result->focusSound = source->focusSound && source->focusSound->aliasName
            ? R_T4Preview_GetSoundAliasList(source->focusSound->aliasName)
            : nullptr;
        result->special = source->special;
        result->cursorPos[0] = source->cursorPos[0];
        if (source->type == T4::ITEM_TYPE_LISTBOX)
            result->typeData.listBox = ConvertListBox(source->typeData.listBox);
        else if ((source->type == T4::ITEM_TYPE_TEXT
            || source->type == T4::ITEM_TYPE_EDITFIELD
            || source->type == T4::ITEM_TYPE_NUMERICFIELD
            || source->type == T4::ITEM_TYPE_SLIDER
            || source->type == T4::ITEM_TYPE_YESNO
            || source->type == T4::ITEM_TYPE_BIND
            || source->type == T4::ITEM_TYPE_VALIDFILEFIELD
            || source->type == T4::ITEM_TYPE_DECIMALFIELD
            || source->type == T4::ITEM_TYPE_UPREDITFIELD)
            && source->typeData.editField)
        {
            auto data = std::make_unique<editFieldDef_s>();
            data->minVal = source->typeData.editField->minVal;
            data->maxVal = source->typeData.editField->maxVal;
            data->defVal = source->typeData.editField->defVal;
            data->range = source->typeData.editField->range;
            data->maxChars = source->typeData.editField->maxChars;
            data->maxCharsGotoNext = source->typeData.editField->maxCharsGotoNext;
            data->maxPaintChars = source->typeData.editField->maxPaintChars;
            data->paintOffset = source->typeData.editField->paintOffset;
            result->typeData.editField = data.get();
            s_editFields.emplace_back(std::move(data));
        }
        else if ((source->type == T4::ITEM_TYPE_MULTI || source->type == T4::ITEM_TYPE_YESNO)
            && source->typeData.multi)
        {
            auto data = std::make_unique<multiDef_s>();
            std::memcpy(data.get(), source->typeData.multi, sizeof(*data));
            result->typeData.multi = data.get();
            s_multiValues.emplace_back(std::move(data));
        }
        else if (source->type == T4::ITEM_TYPE_DVARENUM)
            result->typeData.enumDvarName = source->typeData.enumDvarName;
        else
            result->typeData.data = nullptr;
        result->imageTrack = source->imageTrack;
        CopyStatement(source->visibleExp, result->visibleExp);
        CopyStatement(source->textExp, result->textExp);
        CopyStatement(source->materialExp, result->materialExp);
        CopyStatement(source->rectXExp, result->rectXExp);
        CopyStatement(source->rectYExp, result->rectYExp);
        CopyStatement(source->rectWExp, result->rectWExp);
        CopyStatement(source->rectHExp, result->rectHExp);
        CopyStatement(source->forecolorAExp, result->forecolorAExp);

        itemDef_s *pointer = result.get();
        s_items.emplace_back(std::move(result));
        return pointer;
    }

    menuDef_t *ConvertMenu(const T4::menuDef_t *source)
    {
        if (!source)
            return nullptr;
        if (const auto found = s_convertedMenus.find(source); found != s_convertedMenus.end())
            return found->second;

        auto result = std::make_unique<menuDef_t>();
        ConvertWindow(source->window, result->window);
        result->font = source->font;
        result->fullScreen = source->fullScreen;
        result->itemCount = source->itemCount;
        result->fontIndex = source->fontIndex;
        result->cursorItem[0] = source->cursorItem[0];
        result->fadeCycle = source->fadeCycle;
        result->fadeClamp = source->fadeClamp;
        result->fadeAmount = source->fadeAmount;
        result->fadeInAmount = source->fadeInAmount;
        result->blurRadius = source->blurRadius;
        result->onOpen = source->onOpen;
        result->onClose = source->onClose;
        result->onESC = source->onESC;
        result->onKey = reinterpret_cast<ItemKeyHandler *>(source->onKey);
        CopyStatement(source->visibleExp, result->visibleExp);
        result->allowedBinding = source->allowedBinding;
        result->soundName = source->soundName;
        result->imageTrack = source->imageTrack;
        std::memcpy(result->focusColor, source->focusColor, sizeof(result->focusColor));
        std::memcpy(result->disableColor, source->disableColor, sizeof(result->disableColor));
        CopyStatement(source->rectXExp, result->rectXExp);
        CopyStatement(source->rectYExp, result->rectYExp);
        result->items = nullptr;

        menuDef_t *pointer = result.get();
        s_menus.emplace_back(std::move(result));
        s_convertedMenus.emplace(source, pointer);
        if (source->itemCount > 0 && source->itemCount <= 4096 && source->items)
        {
            pointer->items = new itemDef_s *[static_cast<size_t>(source->itemCount)]{};
            for (int i = 0; i < source->itemCount; ++i)
                pointer->items[i] = ConvertItem(source->items[i], pointer);
        }
        else
            pointer->itemCount = 0;
        return pointer;
    }
}

void DB_T4OatResetFrontendUi()
{
    // Converted menu objects contain pointers into the active T4 Zone. Drop
    // both the cached conversions and their manually allocated pointer arrays
    // before the owning Zone is released.
    s_convertedLists.clear();
    s_convertedMenus.clear();
    s_expressionPointers.clear();
    s_expressionEntries.clear();
    for (const auto &menu : s_menus)
    {
        delete[] menu->items;
        menu->items = nullptr;
        menu->itemCount = 0;
    }
    for (const auto &menuList : s_menuLists)
    {
        delete[] menuList->menus;
        menuList->menus = nullptr;
        menuList->menuCount = 0;
    }
    s_items.clear();
    s_menus.clear();
    s_menuLists.clear();
    s_listBoxes.clear();
    s_editFields.clear();
    s_multiValues.clear();
}

MenuList *DB_T4OatBuildFrontendMenuList(const char *name)
{
    if (!name || !*name)
        return nullptr;
    if (const auto found = s_convertedLists.find(name); found != s_convertedLists.end())
        return found->second;

    const T4::MenuList *source = DB_T4OatFindFrontendMenuList(name);
    if (!source || source->menuCount < 0 || source->menuCount > 4096
        || (source->menuCount && !source->menus))
        return nullptr;

    auto result = std::make_unique<MenuList>();
    result->name = source->name;
    result->menuCount = source->menuCount;
    result->menus = source->menuCount ? new menuDef_t *[static_cast<size_t>(source->menuCount)]{} : nullptr;
    for (int i = 0; i < source->menuCount; ++i)
        result->menus[i] = ConvertMenu(source->menus[i]);

    MenuList *pointer = result.get();
    s_menuLists.emplace_back(std::move(result));
    s_convertedLists.emplace(name, pointer);
    return pointer;
}
