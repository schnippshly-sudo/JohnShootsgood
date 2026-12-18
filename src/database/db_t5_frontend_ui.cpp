#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "db_t5_frontend_ui.h"
#include "db_t5_oat_provider.h"
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <gfx_d3d/r_init.h>
#include <gfx_d3d/r_image.h>
#include <gfx_d3d/r_material.h>
#include <gfx_d3d/r_rendercmds.h>
#include <gfx_d3d/t5_gameplay_world.h>
#include <gfx_d3d/t5_gameplay_session.h>
#include <gfx_d3d/t5_native_images.h>
#include <ui/ui_shared.h>
#include <cgame_mp/cg_local_mp.h>
#include <qcommon/qcommon.h>
#include <universal/q_parse.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
    struct UiMaterial
    {
        Material material{};
        GfxImage image{};
        MaterialTextureDef binding{};
        GfxStateBits state{};
        std::string name;
        DBT5AssetView owner;
    };
    struct UiFont
    {
        Font_s font{};
        std::vector<Glyph> glyphs;
        DBT5AssetView owner;
    };
    std::unordered_map<std::string, std::unique_ptr<UiMaterial>> materials;
    std::unordered_set<std::string> failedMaterials;
    std::unordered_map<const itemDef_s *, const T5::ExpressionStatement *> visibility;
    std::unordered_map<const itemDef_s *, const T5::ExpressionStatement *> textExpressions;
    std::unordered_map<itemDef_s *, const T5::ExpressionStatement *> imageExpressions;
    std::unordered_map<itemDef_s *, std::string> lastImages;
    std::unordered_map<const itemDef_s *, std::string> lastText;
    std::unordered_map<std::string, const char *> localized;
    std::unordered_set<const WeaponDef *> weaponHudResolved;
    std::unique_ptr<T5NativeImages> images;
    std::vector<std::unique_ptr<UiFont>> fonts;
    std::vector<std::unique_ptr<menuDef_t>> menus;
    std::vector<std::unique_ptr<itemDef_s>> items;
    std::vector<std::unique_ptr<listBoxDef_s>> lists;
    std::vector<std::unique_ptr<ItemKeyHandler>> keys;
    std::deque<std::string> strings;
    std::vector<std::shared_ptr<const void>> leases;
    std::unique_ptr<MenuList> menuList;
    std::unique_ptr<DBT5OatAssetProvider> standaloneProvider;
    std::shared_ptr<const T5GameplayWorld> uiWorld;
    DBT5OatAssetProvider *uiProvider = nullptr;
    std::string uiNamespace;
    std::vector<std::string> expressionFunctions;

    const char *Store(std::string text)
    {
        strings.emplace_back(std::move(text));
        return strings.back().c_str();
    }

    bool Resolve(uint32_t type, const char *name, DBT5AssetView &view)
    {
        if (!name || !*name || !uiProvider) return false;
        DBT5ResolutionContext context;
        context.nameSpace = uiNamespace;
        std::string error;
        const bool resolved = uiProvider->Resolve(context, type, name, view, error);
        if (!resolved && type == T5::ASSET_TYPE_MENU)
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "T5 UI lookup %s in %s: %s\n", name, context.nameSpace.c_str(), error.c_str());
        return resolved;
    }

    Material *ConvertMaterial(const T5::Material *source)
    {
        if (!source || !source->info.name || !dx.device || !rgp.whiteMaterial || !rgp.whiteImage ||
            !rgp.whiteMaterial->textureTable || !rgp.whiteMaterial->textureCount) return nullptr;
        const std::string name = source->info.name;
        if (failedMaterials.count(name)) return nullptr;
        const auto found = materials.find(name);
        if (found != materials.end()) return &found->second->material;
        DBT5AssetView materialView, imageView;
        if (!Resolve(T5::ASSET_TYPE_MATERIAL, name.c_str(), materialView)) return nullptr;
        source = materialView.As<T5::Material>();
        if (!source->textureCount || !source->textureTable) return nullptr;
        // The authored pass names its texture by hash. The first table entry
        // is not necessarily the texture sampled by the unlit UI pass.
        const T5::MaterialTextureDef *binding = nullptr;
        const T5::MaterialTechniqueSet *techSet = source->techniqueSet;
        DBT5AssetView techniqueView;
        if (techSet && techSet->name && Resolve(T5::ASSET_TYPE_TECHNIQUE_SET, techSet->name, techniqueView))
            techSet = techniqueView.As<T5::MaterialTechniqueSet>();
        const auto *tech = techSet ? techSet->techniques[T5::TECHNIQUE_UNLIT] : nullptr;
        if (tech && tech->passCount == 1)
        {
            const auto &pass = tech->passArray[0];
            const unsigned count = unsigned(pass.perPrimArgCount) + pass.perObjArgCount + pass.stableArgCount;
            for (unsigned i = 0; pass.args && i < count; ++i)
            {
                const auto &arg = pass.args[i];
                if (arg.type != T5::MTL_ARG_MATERIAL_PIXEL_SAMPLER || arg.dest != 0) continue;
                for (unsigned j = 0; j < source->textureCount; ++j)
                    if (source->textureTable[j].nameHash == arg.u.nameHash)
                        binding = &source->textureTable[j];
                break;
            }
        }
        if (!binding)
            for (unsigned i = 0; i < source->textureCount; ++i)
                if (source->textureTable[i].semantic == T5::TS_2D ||
                    source->textureTable[i].semantic == T5::TS_COLOR_MAP)
                { binding = &source->textureTable[i]; break; }
        if (!binding || binding->semantic == T5::TS_WATER_MAP || !binding->u.image ||
            !binding->u.image->name || !Resolve(T5::ASSET_TYPE_IMAGE, binding->u.image->name, imageView)) return nullptr;
        try
        {
            std::string root, error;
            if (!uiProvider || !uiProvider->DiscoverInstallation(root, error)) return nullptr;
            auto entry = std::make_unique<UiMaterial>();
            entry->name = name;
            entry->owner = materialView;
            if (!images) images = std::make_unique<T5NativeImages>(dx.device, root,
                std::filesystem::temp_directory_path() / "JohnShootsgood" / "T5Ui");
            R_SyncRenderThread();
            const auto &upload = images->Upload(imageView);
            const auto *image = imageView.As<T5::GfxImage>();
            if (image->mapType != T5::MAPTYPE_2D) return nullptr;
            entry->image = *rgp.whiteImage;
            entry->image.name = entry->name.c_str();
            entry->image.texture.map = static_cast<IDirect3DTexture9 *>(upload.texture.Get());
            entry->image.width = image->width;
            entry->image.height = image->height;
            entry->image.depth = 1;
            entry->material = *rgp.whiteMaterial;
            entry->material.info.name = entry->name.c_str();
            entry->state = rgp.whiteMaterial->stateBitsTable[0];
            const unsigned stateIndex = static_cast<unsigned char>(source->stateBitsEntry[T5::TECHNIQUE_UNLIT]);
            if (source->stateBitsTable && stateIndex < source->stateBitsCount)
            {
                entry->state.loadBits[0] = source->stateBitsTable[stateIndex].loadBits.raw[0];
                entry->state.loadBits[1] = source->stateBitsTable[stateIndex].loadBits.raw[1];
            }
            entry->material.stateBitsTable = &entry->state;
            entry->material.stateBitsCount = 1;
            std::fill_n(entry->material.stateBitsEntry, TECHNIQUE_COUNT, 0);
            entry->binding = rgp.whiteMaterial->textureTable[0];
            std::memcpy(&entry->binding.samplerState, &binding->samplerState, 1);
            entry->binding.u.image = &entry->image;
            entry->material.textureTable = &entry->binding;
            entry->material.textureCount = 1;
            auto *result = &entry->material;
            materials.emplace(name, std::move(entry));
            Com_Printf(CON_CHANNEL_GFX, "T5 UI material %s: image=%s technique=%s state=%08x/%08x sampler=%02x.\n",
                name.c_str(), image->name, techSet && techSet->name ? techSet->name : "<none>",
                result->stateBitsTable[0].loadBits[0], result->stateBitsTable[0].loadBits[1], result->textureTable[0].samplerState);
            return result;
        }
        catch (const std::exception &error)
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T5 UI material %s: %s\n", name.c_str(), error.what());
            failedMaterials.insert(name);
            return nullptr;
        }
    }

    int ConvertFont(const char *name)
    {
        if (!name || !*name) return 0;
        for (size_t i = 0; i < fonts.size(); ++i)
            if (fonts[i]->font.fontName && !_stricmp(fonts[i]->font.fontName, name)) return 100 + static_cast<int>(i);
        DBT5AssetView view;
        if (!Resolve(T5::ASSET_TYPE_FONT, name, view)) return 0;
        const auto *source = view.As<T5::Font_s>();
        if (!source->glyphs || source->glyphCount <= 0 || source->glyphCount > 4096) return 0;
        auto result = std::make_unique<UiFont>();
        result->owner = view;
        result->font.fontName = source->fontName;
        result->font.pixelHeight = source->pixelHeight;
        result->font.glyphCount = source->glyphCount;
        result->font.material = ConvertMaterial(source->material);
        if (!result->font.material) return 0;
        result->font.glowMaterial = ConvertMaterial(source->glowMaterial);
        if (!result->font.glowMaterial) result->font.glowMaterial = result->font.material;
        result->glyphs.resize(source->glyphCount);
        for (int i = 0; i < source->glyphCount; ++i)
        {
            const auto &s = source->glyphs[i];
            auto &d = result->glyphs[i];
            d.letter = s.letter; d.x0 = s.x0; d.y0 = s.y0; d.dx = s.dx;
            d.pixelWidth = s.pixelWidth; d.pixelHeight = s.pixelHeight;
            d.s0 = s.s0; d.t0 = s.t0; d.s1 = s.s1; d.t1 = s.t1;
        }
        result->font.glyphs = result->glyphs.data();
        fonts.emplace_back(std::move(result));
        return 99 + static_cast<int>(fonts.size());
    }

    rectDef_s Rect(const T5::rectDef_s &r)
    {
        return {r.x, r.y, r.w, r.h, r.horzAlign, r.vertAlign};
    }

    void Window(const T5::windowDef_t &s, windowDef_t &d)
    {
        d.name = s.name; d.group = s.group; d.rect = Rect(s.rect); d.rectClient = Rect(s.rectClient);
        d.style = s.style; d.border = s.border; d.ownerDraw = s.ownerDraw;
        d.ownerDrawFlags = s.ownerDrawFlags; d.borderSize = s.borderSize;
        d.staticFlags = s.staticFlags; d.dynamicFlags[0] = s.dynamicFlags[0]; d.nextTime = s.nextTime;
        std::copy_n(s.foreColor, 4, d.foreColor); std::copy_n(s.backColor, 4, d.backColor);
        std::copy_n(s.borderColor, 4, d.borderColor); std::copy_n(s.outlineColor, 4, d.outlineColor);
        d.background = ConvertMaterial(s.background);
        // A missing material must not reach the shared draw path as a null
        // handle, which would draw the engine's default checkerboard.
        if (d.style == 3 && !d.background) d.style = 0;
    }

    void AppendAction(std::string &script, const char *action)
    {
        std::string command(action);
        const auto end = command.find_last_not_of(" \t\r\n;");
        if (end == std::string::npos) return;
        command.resize(end + 1);
        if (!script.empty()) script += " ; ";
        script += command;
    }

    // T5 stores named event handlers and linked scripts. Only unconditional
    // actions can be passed to the shared UI script interpreter.
    const char *Event(const T5::GenericEventHandler *events, const char *name)
    {
        std::string result;
        for (auto *e = events; e; e = e->next)
        {
            if (!e->name || _stricmp(e->name, name)) continue;
            for (auto *s = e->eventScript; s; s = s->next)
            {
                if (!s->action || s->prerequisites || s->condition.numRpn) continue;
                AppendAction(result, s->action);
            }
        }
        return result.empty() ? nullptr : Store(std::move(result));
    }

    const char *Text(const char *text)
    {
        if (!text || *text != '@') return text;
        const auto cached = localized.find(text);
        if (cached != localized.end()) return cached->second;
        DBT5AssetView view;
        if (!Resolve(T5::ASSET_TYPE_LOCALIZE_ENTRY, text + 1, view)) return text;
        const char *value = view.As<T5::LocalizeEntry>()->value;
        localized.emplace(text, value);
        return value;
    }

    int UiOperator(int op)
    {
        if (op < 24 || expressionFunctions.empty()) return op;
        const size_t index = static_cast<size_t>(op - 24);
        if (index >= expressionFunctions.size()) return -1;
        const char *name = expressionFunctions[index].c_str();
        // Translate the supported shared UI operations using the title's
        // function table. Unknown functions remain unsupported.
        for (const auto &entry : {
            std::pair{"dvarint", 30}, std::pair{"dvarbool", 31}, std::pair{"dvarfloat", 32},
            std::pair{"dvarstring", 33}, std::pair{"team", 43}, std::pair{"locstring", 64},
            std::pair{"localvarint", 65}, std::pair{"localvarstring", 68}})
            if (!_stricmp(name, entry.first)) return entry.second;
        return -1;
    }

    // T5 stores expressions in postfix form. Evaluate the string and dvar
    // operations used by the in-game selection menus against current dvars.
    bool EvaluateString(const T5::ExpressionStatement &expression, std::string &result)
    {
        if (!expression.rpn || expression.numRpn <= 0 || expression.numRpn > 256) return false;
        std::vector<std::string> stack;
        for (int i = 0; i < expression.numRpn; ++i)
        {
            const auto &r = expression.rpn[i];
            if (r.type == T5::RPN_END) break;
            if (r.type == T5::RPN_CONSTANT)
            {
                const auto &v = r.data.constant;
                if (v.dataType == T5::VAL_STRING) stack.emplace_back(v.internals.string ? v.internals.string : "");
                else if (v.dataType == T5::VAL_INT) stack.emplace_back(std::to_string(v.internals.intVal));
                else if (v.dataType == T5::VAL_FLOAT) stack.emplace_back(std::to_string(v.internals.floatVal));
                else return false;
            }
            else if (r.type == T5::RPN_CMD_IDX)
            {
                const int op = UiOperator(r.data.cmdIdx);
                if (op == 33 || op == 68)
                {
                    if (stack.empty()) return false;
                    const char *name = stack.back().c_str();
                    std::string value;
                    if (op == 33) value = Dvar_FindVar(name) ? Dvar_GetVariantString(name) : "";
                    else if (auto *var = UILocalVar_Find(&cgDC[0].localVars, name))
                    {
                        char buffer[256]{};
                        value = UILocalVar_GetString(var->table, buffer, sizeof(buffer));
                    }
                    stack.back() = std::move(value);
                }
                else if (op == T5::OP_PLUS)
                {
                    if (stack.size() < 2) return false;
                    std::string right = std::move(stack.back());
                    stack.pop_back();
                    stack.back() += right;
                }
                else if (op == 64 && stack.size() == 1 && !stack.back().empty() && stack.back()[0] == '@')
                {
                    // Some authored label expressions wrap a localized key
                    // in a presentation operator. The key remains usable.
                }
                else return false;
            }
            else return false;
        }
        if (stack.size() != 1) return false;
        result = std::move(stack.back());
        return true;
    }

    ItemKeyHandler *Keys(const T5::ItemKeyHandler *source)
    {
        ItemKeyHandler *head = nullptr, **tail = &head;
        for (int n = 0; source && n < 256; ++n, source = source->next)
        {
            std::string script;
            for (auto *s = source->keyScript; s; s = s->next)
                if (s->action && !s->prerequisites && !s->condition.numRpn) AppendAction(script, s->action);
            if (script.empty()) continue;
            auto key = std::make_unique<ItemKeyHandler>();
            key->key = source->key; key->action = Store(std::move(script));
            *tail = key.get(); tail = &key->next;
            keys.emplace_back(std::move(key));
        }
        return head;
    }

    itemDef_s *Item(const T5::itemDef_s *s, menuDef_t *parent, int font)
    {
        if (!s) return nullptr;
        auto item = std::make_unique<itemDef_s>();
        auto &d = *item;
        if (s->visibleExp.numRpn) visibility.emplace(&d, &s->visibleExp);
        Window(s->window, d.window);
        d.parent = parent; d.dvar = s->dvar; d.dvarTest = s->dvarTest;
        d.dataType = s->dataType;
        d.enableDvar = s->enableDvar; d.dvarFlags = s->dvarFlags; d.imageTrack = s->imageTrack;
        d.action = Event(s->onEvent, "action"); d.onFocus = Event(s->onEvent, "onFocus");
        d.leaveFocus = Event(s->onEvent, "leaveFocus"); d.mouseEnter = Event(s->onEvent, "mouseEnter");
        d.mouseExit = Event(s->onEvent, "mouseExit"); d.mouseEnterText = Event(s->onEvent, "mouseEnterText");
        d.mouseExitText = Event(s->onEvent, "mouseExitText");
        d.onKey = Keys(s->type == T5::ITEM_TYPE_TEXT && s->typeData.textDef &&
            s->typeData.textDef->textTypeData.focusItemDef ? s->typeData.textDef->textTypeData.focusItemDef->onKey : nullptr);
        d.fontEnum = font;
        if (s->type == T5::ITEM_TYPE_TEXT || s->type == T5::ITEM_TYPE_BUTTON ||
            s->type == T5::ITEM_TYPE_LISTBOX || s->type == T5::ITEM_TYPE_EDITFIELD ||
            s->type == T5::ITEM_TYPE_NUMERICFIELD || s->type == T5::ITEM_TYPE_SLIDER ||
            s->type == T5::ITEM_TYPE_YESNO || s->type == T5::ITEM_TYPE_MULTI ||
            s->type == T5::ITEM_TYPE_BIND || s->type == T5::ITEM_TYPE_DVARENUM)
        {
            const auto *text = s->typeData.textDef;
            if (text)
            {
                d.textRect[0] = Rect(text->textRect[0]); d.alignment = text->alignment;
                d.textAlignMode = text->textAlignMode; d.textalignx = text->textalignx;
                d.textaligny = text->textaligny; d.textscale = text->textscale;
                d.textStyle = text->textStyle; d.text = Text(text->text); d.itemFlags = 0;
                if (!d.text && text->textExpData)
                    textExpressions.emplace(&d, &text->textExpData->textExp);
                const char *fontName = text->fontEnum == 2 ? "fonts/bigFont" :
                    text->fontEnum == 3 ? "fonts/smallFont" : text->fontEnum == 4 ? "fonts/boldFont" :
                    text->fontEnum == 5 ? "fonts/consoleFont" : nullptr;
                if (fontName) d.fontEnum = ConvertFont(fontName);
                if (text->textTypeData.focusItemDef)
                    d.onKey = Keys(text->textTypeData.focusItemDef->onKey);
            }
        }
        // The shared runtime uses different numeric item types from T5.
        switch (s->type)
        {
        case T5::ITEM_TYPE_IMAGE:
        {
            d.type = d.action ? 1 : 0;
            const auto *image = s->typeData.imageDef;
            if (image && image->materialExp.numRpn > 0)
                imageExpressions.emplace(&d, &image->materialExp);
            break;
        }
        case T5::ITEM_TYPE_TEXT: d.type = d.action ? 1 : 0; break;
        case T5::ITEM_TYPE_BUTTON: d.type = 1; break;
        case T5::ITEM_TYPE_LISTBOX:
        {
            d.type = 6;
            const auto *text = s->typeData.textDef;
            const auto *focus = text ? text->textTypeData.focusItemDef : nullptr;
            const auto *box = focus ? focus->focusTypeData.listBox : nullptr;
            if (box)
            {
                auto b = std::make_unique<listBoxDef_s>();
                b->mousePos = box->mousePos; b->startPos[0] = box->startPos[0]; b->endPos[0] = box->endPos[0];
                b->drawPadding = box->drawPadding; b->elementWidth = box->elementWidth;
                b->elementHeight = box->elementHeight; b->numColumns = (std::min)(box->numColumns, 16);
                b->notselectable = box->notselectable; b->noScrollBars = box->noScrollBars; b->usePaging = box->usePaging;
                for (int i = 0; i < b->numColumns; ++i)
                {
                    b->columnInfo[i].pos = box->columnInfo[i].rect.x;
                    b->columnInfo[i].width = box->columnInfo[i].rect.w;
                    b->columnInfo[i].maxChars = box->columnInfo[i].maxChars;
                }
                std::copy_n(box->selectBorder, 4, b->selectBorder); std::copy_n(box->disableColor, 4, b->disableColor);
                b->selectIcon = ConvertMaterial(box->selectIcon); d.typeData.listBox = b.get();
                lists.emplace_back(std::move(b));
            }
            else d.type = 0;
            break;
        }
        case T5::ITEM_TYPE_EDITFIELD: d.type = 4; break;
        case T5::ITEM_TYPE_NUMERICFIELD: d.type = 0x10; break;
        case T5::ITEM_TYPE_SLIDER: d.type = 10; break;
        case T5::ITEM_TYPE_YESNO: d.type = 0xB; break;
        case T5::ITEM_TYPE_MULTI: d.type = 0xC; break;
        case T5::ITEM_TYPE_DVARENUM: d.type = 0xD; break;
        case T5::ITEM_TYPE_BIND: d.type = 0xE; break;
        default: d.type = d.action ? 1 : 0; break;
        }
        d.dataType = d.type;
        auto *result = item.get();
        items.emplace_back(std::move(item));
        return result;
    }

    menuDef_t *Menu(const T5::menuDef_t *s)
    {
        if (!s || s->itemCount < 0 || s->itemCount > 2048 || (s->itemCount && !s->items)) return nullptr;
        auto menu = std::make_unique<menuDef_t>();
        auto &d = *menu;
        Window(s->window, d.window);
        d.font = s->font; d.fullScreen = s->fullScreen;
        d.fontIndex = ConvertFont(s->font && *s->font ? s->font : "fonts/normalFont");
        d.cursorItem[0] = s->cursorItem[0]; d.fadeCycle = s->fadeCycle; d.fadeClamp = s->fadeClamp;
        d.fadeAmount = s->fadeAmount; d.fadeInAmount = s->fadeInAmount; d.blurRadius = s->blurRadius;
        d.onOpen = Event(s->onEvent, "onOpen"); d.onClose = Event(s->onEvent, "onClose");
        d.onESC = Event(s->onEvent, "onESC"); d.onKey = Keys(s->onKey);
        d.allowedBinding = s->allowedBinding; d.soundName = s->soundName; d.imageTrack = s->imageTrack;
        std::copy_n(s->focusColor, 4, d.focusColor); std::copy_n(s->disableColor, 4, d.disableColor);
        d.itemCount = s->itemCount;
        d.items = d.itemCount ? new itemDef_s *[d.itemCount]{} : nullptr;
        std::unordered_set<std::string> teamChoices;
        for (int i = 0; i < d.itemCount; ++i)
        {
            auto *item=d.items[i]=Item(s->items[i], &d, d.fontIndex);
            if (item && s->window.name && !strcmp(s->window.name, "team_marinesopfor") && item->action)
            {
                for (const char *choice : {"axis", "allies", "autoassign", "spectator"})
                {
                    const std::string response = std::string("scriptMenuResponse \"") + choice + "\"";
                    if (!strstr(item->action, response.c_str())) continue;
                    if (teamChoices.insert(choice).second)
                    {
                        visibility.erase(item);
                        item->dvarFlags &= ~0xF;
                        item->window.dynamicFlags[0] |= 4;
                    }
                    else item->window.dynamicFlags[0] &= ~4;
                    break;
                }
            }
            if(!item || !s->window.name || strcmp(s->window.name,"changeclass") || !item->action) continue;
            const char *action=item->action;
            const bool supported=strstr(action,"scriptMenuResponse \"smg_mp,0\"") ||
                strstr(action,"scriptMenuResponse \"assault_mp,0\"") || strstr(action,"scriptMenuResponse \"back\"");
            if(supported)
            {
                // The native online menu gates these defaults on rank and
                // player data. Both are available in the local TDM ruleset.
                visibility.erase(item);
                item->dvarFlags &= ~0xF;
                item->window.dynamicFlags[0] |= 4;
            }
            else if(strstr(action,"scriptMenuResponse"))
                item->window.dynamicFlags[0] &= ~4;
        }
        auto *result = menu.get();
        menus.emplace_back(std::move(menu));
        return result;
    }
}

MenuList *DB_T5BuildIngameMenus()
{
    if (menuList) return menuList.get();
    // UI ownership follows the selected gameplay title. A T5 rules session
    // can use a BSP from another generation, so it may have no T5 world.
    uiWorld = T5GameplaySession::Snapshot();
    const auto config = DBT5OatAssetProvider::MapSessionConfig(Dvar_GetString("mapname"));
    if (uiWorld && config)
    {
        uiProvider = &uiWorld->RenderProvider();
        uiNamespace = config->nameSpace;
    }
    else
    {
        standaloneProvider = std::make_unique<DBT5OatAssetProvider>();
        std::string root, error;
        if (!standaloneProvider->DiscoverInstallation(root, error))
        {
            Com_PrintWarning(CON_CHANNEL_UI, "T5 UI installation unavailable: %s\n", error.c_str());
            standaloneProvider.reset();
            return nullptr;
        }
        uiNamespace = "t5_ingame_ui";
        // The authored in-game menus live in common_mp. The code and UI
        // zones supply their fonts, materials and localized overrides.
        for (const auto &zone : {
            std::pair{"code_pre_gfx_mp.ff", 51}, std::pair{"en_code_pre_gfx_mp.ff", 1},
            std::pair{"common_mp.ff", 61}, std::pair{"en_common_mp.ff", 11},
            std::pair{"code_post_gfx_mp.ff", 51}, std::pair{"en_code_post_gfx_mp.ff", 1},
            std::pair{"patch_mp.ff", 59}, std::pair{"en_patch_mp.ff", 9},
            std::pair{"ui_mp.ff", 61}, std::pair{"en_ui_mp.ff", 11}, std::pair{"patch_ui_mp.ff", 69}})
        {
            const auto path = std::filesystem::path(root) / "zone" /
                (!strncmp(zone.first, "en_", 3) ? "english" : "Common") / zone.first;
            DBT5ZoneRecord loaded;
            if (!standaloneProvider->LoadZone(uiNamespace, path.string(), zone.second, loaded, error))
            {
                Com_PrintWarning(CON_CHANNEL_UI, "T5 UI zone %s unavailable: %s\n", zone.first, error.c_str());
                standaloneProvider.reset();
                return nullptr;
            }
        }
        uiProvider = standaloneProvider.get();
    }
    leases = uiProvider->RetainNamespace(uiNamespace);
    // Serialized function indices are defined by the title's raw function
    // list and can differ from the shared engine's operator numbers.
    {
        DBT5AssetView functions;
        std::string contents, error;
        if (Resolve(T5::ASSET_TYPE_RAWFILE, "expressions/functions.txt", functions) &&
            uiProvider->ReadRawFile(functions, contents, error))
        {
            const char *input = contents.c_str();
            Com_BeginParseSession("T5 expressions/functions.txt");
            while (const char *token = Com_Parse(&input)->token)
            {
                if (!*token) break;
                expressionFunctions.emplace_back(token);
            }
            Com_EndParseSession();
            Com_Printf(CON_CHANNEL_UI, "T5 UI expression function list loaded (%u entries).\n",
                static_cast<unsigned>(expressionFunctions.size()));
        }
        else Com_PrintWarning(CON_CHANNEL_UI, "T5 UI expression function list unavailable: %s\n", error.c_str());
    }
    if (std::getenv("JSG_T5_HUD_INVENTORY"))
    {
        for (const auto &zone : uiProvider->ListZones(uiNamespace))
            for (const auto &asset : uiProvider->EnumerateAssets(zone.zoneId))
            {
                std::string name = asset.identity.normalizedName;
                if ((asset.identity.generationAssetType == T5::ASSET_TYPE_MENU ||
                     asset.identity.generationAssetType == T5::ASSET_TYPE_RAWFILE) &&
                    (name.find("hud") != std::string::npos || name.find("compass") != std::string::npos ||
                     name.find("scoreboard") != std::string::npos))
                    Com_Printf(CON_CHANNEL_UI, "T5 HUD asset type=%u zone=%s name=%s\n",
                        asset.identity.generationAssetType, zone.zoneName.c_str(), asset.rawName.c_str());
            }
    }
    R_SyncRenderThread();
    std::vector<menuDef_t *> converted;
    std::unordered_set<std::string> registeredNames;
    // The native multiplayer HUD loader registers these authored menu lists.
    // The HUD element renderer and game rules determine which elements paint.
    for (const char *name : {"ui_mp/hud_hardcore.txt", "ui_mp/hud_spectator.txt",
             "ui_mp/hud.txt", "ui_mp/hud_tdm.txt", "ui_mp/hud_popups.txt", "ui_mp/hud_demo.txt"})
    {
        DBT5AssetView view;
        if (!Resolve(T5::ASSET_TYPE_MENULIST, name, view)) continue;
        const auto *list = view.As<T5::MenuList>();
        if (!list || list->menuCount < 0 || list->menuCount > 512 || (list->menuCount && !list->menus))
            continue;
        for (int i = 0; i < list->menuCount; ++i)
        {
            const auto *source = list->menus[i];
            if (!source || !source->window.name) continue;
            std::string key = source->window.name;
            std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            if (!registeredNames.insert(key).second) continue;
            if (auto *menu = Menu(source)) converted.push_back(menu);
        }
        Com_Printf(CON_CHANNEL_UI, "T5 HUD menu list %s loaded from zone %llu (%d menus).\n",
            name, static_cast<unsigned long long>(view.handle.zoneId), list->menuCount);
    }
    for (const char *name : {"team_marinesopfor", "changeclass_offline", "changeclass", "changeclass_marines", "changeclass_opfor"})
    {
        DBT5AssetView view;
        if (!Resolve(T5::ASSET_TYPE_MENU, name, view))
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "T5 UI menu %s could not be resolved.\n", name);
            continue;
        }
        if (auto *menu = Menu(view.As<T5::menuDef_t>()))
        {
            converted.push_back(menu);
            if (std::getenv("JSG_T5_MENU_INVENTORY"))
                for (int i=0;i<menu->itemCount;++i)
                {
                    const auto *item=menu->items[i];
                    if (item && item->action && *item->action)
                        Com_Printf(CON_CHANNEL_UI,"T5 menu action %s[%d] %s text=%s flags=%x dvarFlags=%x\n",
                            name,i,item->action,item->text?item->text:"<expression>",item->window.dynamicFlags[0],item->dvarFlags);
                }
            Com_Printf(CON_CHANNEL_UI, "T5 UI menu %s loaded from zone %llu (%d items).\n",
                name, static_cast<unsigned long long>(view.handle.zoneId), menu->itemCount);
        }
    }
    if (converted.empty()) return nullptr;
    if (images) images->FlushInventory();
    menuList = std::make_unique<MenuList>();
    menuList->name = "t5_ingame"; menuList->menuCount = static_cast<int>(converted.size());
    menuList->menus = new menuDef_t *[converted.size()];
    std::copy(converted.begin(), converted.end(), menuList->menus);
    return menuList.get();
}

Font_s *DB_T5UiFontForIndex(int index)
{
    return index >= 100 && static_cast<size_t>(index - 100) < fonts.size() ? &fonts[index - 100]->font : nullptr;
}

void DB_T5UiApplyWeaponHud(WeaponDef *weapon)
{
    if (!weapon || !weapon->szInternalName || strncmp(weapon->szInternalName, "t5:", 3) ||
        !uiProvider || weaponHudResolved.count(weapon))
        return;
    DBT5AssetView view;
    if (!Resolve(T5::ASSET_TYPE_WEAPON, weapon->szInternalName + 3, view))
    {
        weaponHudResolved.insert(weapon);
        Com_PrintWarning(CON_CHANNEL_UI, "T5 HUD weapon asset %s could not be resolved in %s.\n",
            weapon->szInternalName, uiNamespace.c_str());
        return;
    }
    const auto *variant = view.As<T5::WeaponVariantDef>();
    const auto *source = variant ? variant->weapDef : nullptr;
    if (!source)
    {
        weaponHudResolved.insert(weapon);
        Com_PrintWarning(CON_CHANNEL_UI, "T5 HUD weapon %s has no definition.\n", weapon->szInternalName);
        return;
    }
    // Keep the converted materials in the same title-scoped cache as the
    // native menus. The shared reticle renderer consumes their authored sizes.
    weapon->reticleCenter = ConvertMaterial(source->reticleCenter);
    weapon->reticleSide = ConvertMaterial(source->reticleSide);
    weapon->iReticleCenterSize = source->iReticleCenterSize;
    weapon->iReticleSideSize = source->iReticleSideSize;
    weapon->iReticleMinOfs = source->iReticleMinOfs;
    weapon->hudIcon = ConvertMaterial(source->hudIcon);
    weapon->ammoCounterIcon = ConvertMaterial(source->ammoCounterIcon);
    weaponHudResolved.insert(weapon);
    if ((source->reticleCenter && !weapon->reticleCenter) || (source->reticleSide && !weapon->reticleSide) ||
        (source->hudIcon && !weapon->hudIcon) || (source->ammoCounterIcon && !weapon->ammoCounterIcon))
        Com_PrintWarning(CON_CHANNEL_UI, "T5 HUD materials incomplete for %s in zone %llu.\n",
            weapon->szInternalName, static_cast<unsigned long long>(view.handle.zoneId));
}

bool DB_T5IsUiMenu(const menuDef_t *menu)
{
    return std::any_of(menus.begin(), menus.end(), [menu](const auto &entry) { return entry.get() == menu; });
}

const char *DB_T5UiItemText(int localClientNum, itemDef_s *item)
{
    const auto found = textExpressions.find(item);
    if (found == textExpressions.end()) return nullptr;
    std::string value;
    if (!EvaluateString(*found->second, value)) value.clear();
    const char *translated = value.empty() ? "" : Text(value.c_str());
    auto &previous = lastText[item];
    if (previous != translated)
    {
        previous = translated;
        item->textRect[localClientNum].w = 0;
    }
    return previous.c_str();
}

void DB_T5UiUpdateItemMaterial(itemDef_s *item)
{
    const auto found = imageExpressions.find(item);
    if (found == imageExpressions.end()) return;
    std::string name;
    const bool evaluated = EvaluateString(*found->second, name);
    auto previous = lastImages.find(item);
    if (previous != lastImages.end() && previous->second == name) return;
    lastImages[item] = name;
    item->window.background = nullptr;
    item->window.style = 0;
    if (!evaluated) return;
    if (name.empty()) return;
    DBT5AssetView view;
    if (Resolve(T5::ASSET_TYPE_MATERIAL, name.c_str(), view))
        item->window.background = ConvertMaterial(view.As<T5::Material>());
    if (item->window.background) item->window.style = 3;
}

bool DB_T5UiItemVisible(int localClientNum, const itemDef_s *item)
{
    const auto found = visibility.find(item);
    if (found == visibility.end()) return true;
    const auto &exp = *found->second;
    if (!exp.rpn || exp.numRpn <= 0 || exp.numRpn > 256) return false;
    struct Value
    {
        std::string text;
        double number = 0;
        bool string = false;
        bool truth() const { return string ? !text.empty() : number != 0; }
    };
    std::vector<Value> stack;
    auto numeric = [](double n) { return Value{{}, n, false}; };
    auto string = [](const char *s) { return Value{s ? s : "", 0, true}; };
    for (int i = 0; i < exp.numRpn; ++i)
    {
        const auto &r = exp.rpn[i];
        if (r.type == T5::RPN_END) break;
        if (r.type == T5::RPN_CONSTANT)
        {
            const auto &v = r.data.constant;
            if (v.dataType == T5::VAL_STRING) stack.push_back(string(v.internals.string));
            else if (v.dataType == T5::VAL_INT) stack.push_back(numeric(v.internals.intVal));
            else if (v.dataType == T5::VAL_FLOAT) stack.push_back(numeric(v.internals.floatVal));
            else return false;
            continue;
        }
        if (r.type != T5::RPN_CMD_IDX) return false;
        const int op = UiOperator(r.data.cmdIdx);
        if (op == 30 || op == 31 || op == 32 || op == 33 || op == 43 || op == 65 || op == 68)
        {
            if (stack.empty() || !stack.back().string) return false;
            const std::string name = stack.back().text;
            if (op >= 30 && op <= 33)
            {
                if (op == 33) stack.back() = string(Dvar_FindVar(name.c_str()) ? Dvar_GetVariantString(name.c_str()) : "");
                else if (op == 31 && !_stricmp(name.c_str(), "ui_allow_teamchange")) stack.back() = numeric(1);
                else stack.back() = numeric(Dvar_FindVar(name.c_str()) ? atof(Dvar_GetVariantString(name.c_str())) : 0);
            }
            else if (op == 43)
            {
                const cg_s *cg = CG_GetLocalClientGlobals(localClientNum);
                const auto &info = cg->bgs.clientinfo[cg->clientNum];
                const team_t team = info.infoValid ? info.team : TEAM_FREE;
                stack.back() = string(team == TEAM_AXIS ? "TEAM_AXIS" : team == TEAM_ALLIES ? "TEAM_ALLIES" :
                    team == TEAM_SPECTATOR ? "TEAM_SPECTATOR" : "TEAM_FREE");
            }
            else
            {
                const auto *var = UILocalVar_Find(&cgDC[localClientNum].localVars, name.c_str());
                if (op == 65) stack.back() = numeric(var ? UILocalVar_GetInt(var->table).integer : 0);
                else
                {
                    char buffer[256]{};
                    stack.back() = string(var ? UILocalVar_GetString(var->table, buffer, sizeof(buffer)) : "");
                }
            }
        }
        else if (op == T5::OP_NEG)
        {
            if (stack.empty()) return false;
            stack.back() = numeric(!stack.back().truth());
        }
        else if (op == T5::OP_EQ || op == T5::OP_NOTEQ || op == T5::OP_LOGAND || op == T5::OP_LOGOR ||
            op == T5::OP_SMALLER || op == T5::OP_SMALLEREQ || op == T5::OP_GREATER || op == T5::OP_GREATEREQ)
        {
            if (stack.size() < 2) return false;
            Value b = std::move(stack.back()); stack.pop_back();
            Value a = std::move(stack.back());
            const int cmp = a.string && b.string ? _stricmp(a.text.c_str(), b.text.c_str()) :
                (a.number > b.number) - (a.number < b.number);
            bool result = false;
            switch (op)
            {
            case T5::OP_EQ: result = cmp == 0; break;
            case T5::OP_NOTEQ: result = cmp != 0; break;
            case T5::OP_LOGAND: result = a.truth() && b.truth(); break;
            case T5::OP_LOGOR: result = a.truth() || b.truth(); break;
            case T5::OP_SMALLER: result = cmp < 0; break;
            case T5::OP_SMALLEREQ: result = cmp <= 0; break;
            case T5::OP_GREATER: result = cmp > 0; break;
            case T5::OP_GREATEREQ: result = cmp >= 0; break;
            }
            stack.back() = numeric(result);
        }
        else return false;
    }
    return stack.size() == 1 && stack.back().truth();
}

void DB_T5ResetUi()
{
    if (!materials.empty()) R_SyncRenderThread();
    if (menuList) delete[] menuList->menus;
    menuList.reset();
    for (auto &menu : menus) delete[] menu->items;
    visibility.clear(); textExpressions.clear(); imageExpressions.clear(); lastImages.clear(); lastText.clear(); localized.clear();
    menus.clear(); items.clear(); lists.clear(); keys.clear(); strings.clear();
    weaponHudResolved.clear();
    fonts.clear(); materials.clear(); failedMaterials.clear(); images.reset(); leases.clear();
    expressionFunctions.clear(); uiProvider = nullptr; uiNamespace.clear(); standaloneProvider.reset(); uiWorld.reset();
}
