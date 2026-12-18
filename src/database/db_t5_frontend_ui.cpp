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
        std::string key = text + 1;
        std::transform(key.begin(), key.end(), key.begin(),
            [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (!Resolve(T5::ASSET_TYPE_LOCALIZE_ENTRY, key.c_str(), view))
        {
            // Some authored headings append _CAPS to a faction's short key.
            // Use the localized short name when the language has no caps entry.
            if (key.size() > 5 && key.compare(key.size() - 5, 5, "_CAPS") == 0)
            {
                const std::string base = key.substr(0, key.size() - 5);
                if (Resolve(T5::ASSET_TYPE_LOCALIZE_ENTRY, base.c_str(), view))
                {
                    const char *value = view.As<T5::LocalizeEntry>()->value;
                    if (value)
                    {
                        std::string upper(value);
                        std::transform(upper.begin(), upper.end(), upper.begin(),
                            [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                        const char *stored = Store(std::move(upper));
                        localized.emplace(text, stored);
                        return stored;
                    }
                }
            }
            return text;
        }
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
            std::pair{"localvarint", 65}, std::pair{"localvarstring", 68},
            std::pair{"menuhasfocus", 70}, std::pair{"getitemindex", 71},
            std::pair{"isitemlocked", 72}, std::pair{"select", 73}, std::pair{"getfeedercount", 74}})
            if (!_stricmp(name, entry.first)) return entry.second;
        return -1;
    }

    std::string DescribeExpression(const T5::ExpressionStatement *expression)
    {
        if (!expression || !expression->rpn || expression->numRpn > 256) return "";
        std::string result;
        for (int i = 0; i < expression->numRpn; ++i)
        {
            const auto &r = expression->rpn[i];
            if (r.type == T5::RPN_END) break;
            if (!result.empty()) result += " ";
            if (r.type == T5::RPN_CONSTANT)
            {
                const auto &v = r.data.constant;
                if (v.dataType == T5::VAL_STRING) result += std::string("\"") + (v.internals.string ? v.internals.string : "") + "\"";
                else if (v.dataType == T5::VAL_INT) result += std::to_string(v.internals.intVal);
                else result += "<value>";
            }
            else if (r.type == T5::RPN_CMD_IDX)
            {
                const int op = r.data.cmdIdx;
                result += op >= 24 && size_t(op - 24) < expressionFunctions.size()
                    ? expressionFunctions[op - 24] : ("op" + std::to_string(op));
            }
            else result += "<command>";
        }
        return result;
    }

    struct ExpressionValue
    {
        std::string text;
        double number = 0;
        bool isString = false;
        std::vector<std::string> args;
        bool Truth() const { return isString ? !text.empty() : number != 0; }
        std::string String() const { return isString ? text : std::to_string(static_cast<int>(number)); }
    };

    bool EvaluateExpression(const T5::ExpressionStatement &expression, int client, ExpressionValue &result)
    {
        if (!expression.rpn || expression.numRpn <= 0 || expression.numRpn > 256) return false;
        std::vector<ExpressionValue> stack;
        auto number = [](double value) { return ExpressionValue{{}, value, false}; };
        auto string = [](std::string value) { return ExpressionValue{std::move(value), 0, true}; };
        for (int i = 0; i < expression.numRpn; ++i)
        {
            const auto &r = expression.rpn[i];
            if (r.type == T5::RPN_END) break;
            if (r.type == T5::RPN_CONSTANT)
            {
                const auto &v = r.data.constant;
                if (v.dataType == T5::VAL_STRING) stack.push_back(string(v.internals.string ? v.internals.string : ""));
                else if (v.dataType == T5::VAL_INT) stack.push_back(number(v.internals.intVal));
                else if (v.dataType == T5::VAL_FLOAT) stack.push_back(number(v.internals.floatVal));
                else return false;
                continue;
            }
            if (r.type != T5::RPN_CMD_IDX) return false;
            const int op = UiOperator(r.data.cmdIdx);
            if (op == 70)
            {
                stack.push_back(number(cgDC[client].openMenuCount > 0));
                continue;
            }
            if (op == 73)
            {
                if (stack.size() < 3) return false;
                auto no = std::move(stack.back()); stack.pop_back();
                auto yes = std::move(stack.back()); stack.pop_back();
                const bool condition = stack.back().Truth();
                stack.back() = condition ? std::move(yes) : std::move(no);
                continue;
            }
            if ((op >= 30 && op <= 33) || op == 43 || op == 64 || op == 65 || op == 68 ||
                op == 71 || op == 72 || op == 74)
            {
                if (stack.empty()) return false;
                const std::string name = stack.back().String();
                if (op == 33)
                    stack.back() = string(Dvar_FindVar(name.c_str()) ? Dvar_GetVariantString(name.c_str()) : "");
                else if (op >= 30 && op <= 32)
                {
                    const bool enabled = !_stricmp(name.c_str(), "ui_allow_teamchange") ||
                        !_stricmp(name.c_str(), "scr_game_spectatetype");
                    stack.back() = number(enabled ? 1 : Dvar_FindVar(name.c_str()) ? atof(Dvar_GetVariantString(name.c_str())) : 0);
                }
                else if (op == 43)
                {
                    const cg_s *cg = CG_GetLocalClientGlobals(client);
                    const int selection = cg->nextSnap ? cg->nextSnap->ps.jsgT5Selection : JSG_T5_UNASSIGNED;
                    stack.back() = string(selection == JSG_T5_AXIS_SELECTED || selection == JSG_T5_AXIS_PLAYING ? "TEAM_AXIS" :
                        selection == JSG_T5_ALLIES_SELECTED || selection == JSG_T5_ALLIES_PLAYING ? "TEAM_ALLIES" :
                        selection == JSG_T5_SPECTATING ? "TEAM_SPECTATOR" : "TEAM_FREE");
                }
                else if (op == 64)
                {
                    const std::string key = name.empty() || name[0] == '@' ? name : "@" + name;
                    std::string localizedText = Text(key.c_str());
                    for (size_t n = 1; n < stack.back().args.size(); ++n)
                    {
                        const std::string token = "&&" + std::to_string(n);
                        const auto pos = localizedText.find(token);
                        if (pos != std::string::npos) localizedText.replace(pos, token.size(), stack.back().args[n]);
                    }
                    stack.back() = string(std::move(localizedText));
                }
                else if (op == 65 || op == 68)
                {
                    const auto *var = UILocalVar_Find(&cgDC[client].localVars, name.c_str());
                    if (op == 65) stack.back() = number(var ? UILocalVar_GetInt(var->table).integer : 0);
                    else
                    {
                        char buffer[256]{};
                        stack.back() = string(var ? UILocalVar_GetString(var->table, buffer, sizeof(buffer)) : "");
                    }
                }
                else if (op == 71) stack.back() = string(name);
                else if (op == 72)
                {
                    // Local TDM offers the two authored default classes. Custom
                    // classes and prestige unlocks remain unavailable.
                    const bool locked = name.rfind("FEATURE_", 0) == 0;
                    stack.back() = number(locked);
                }
                else if (op == 74)
                {
                    const cg_s *cg = CG_GetLocalClientGlobals(client);
                    int count = 0;
                    for (int n = 0; n < MAX_CLIENTS; ++n)
                    {
                        const auto &info = cg->bgs.clientinfo[n];
                        if (info.infoValid && ((name == "ingameplayerlist_allies" && info.team == TEAM_ALLIES) ||
                            (name == "ingameplayerlist_axis" && info.team == TEAM_AXIS) ||
                            (name == "ingameplayerlist_ffa" && info.team == TEAM_FREE))) ++count;
                    }
                    stack.back() = number(count);
                }
                continue;
            }
            if (op == T5::OP_NEG)
            {
                if (stack.empty()) return false;
                stack.back() = number(!stack.back().Truth());
                continue;
            }
            if (stack.size() < 2) return false;
            auto b = std::move(stack.back()); stack.pop_back();
            auto a = std::move(stack.back());
            if (op == T5::OP_PLUS)
                stack.back() = a.isString || b.isString ? string(a.String() + b.String()) : number(a.number + b.number);
            else if (op == T5::OP_COMMA)
            {
                if (a.args.empty()) a.args.push_back(a.String());
                a.args.push_back(b.String());
                a.text = a.args.front();
                a.isString = true;
                stack.back() = std::move(a);
            }
            else
            {
                const int cmp = a.isString && b.isString ? _stricmp(a.text.c_str(), b.text.c_str()) :
                    (a.number > b.number) - (a.number < b.number);
                bool value;
                switch (op)
                {
                case T5::OP_EQ: value = cmp == 0; break;
                case T5::OP_NOTEQ: value = cmp != 0; break;
                case T5::OP_LOGAND: value = a.Truth() && b.Truth(); break;
                case T5::OP_LOGOR: value = a.Truth() || b.Truth(); break;
                case T5::OP_SMALLER: value = cmp < 0; break;
                case T5::OP_SMALLEREQ: value = cmp <= 0; break;
                case T5::OP_GREATER: value = cmp > 0; break;
                case T5::OP_GREATEREQ: value = cmp >= 0; break;
                default: return false;
                }
                stack.back() = number(value);
            }
        }
        if (stack.size() != 1) return false;
        result = std::move(stack.back());
        return true;
    }

    bool EvaluateString(const T5::ExpressionStatement &expression, std::string &result)
    {
        ExpressionValue value;
        if (!EvaluateExpression(expression, 0, value)) return false;
        result = value.String();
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
        // Keep the authored rows visible and use the shared disabled-item
        // behavior for classes whose loadouts are not implemented yet.
        if (d.action && (strstr(d.action, "scriptMenuResponse \"cqb_mp,0\"") ||
            strstr(d.action, "scriptMenuResponse \"lmg_mp,0\"") ||
            strstr(d.action, "scriptMenuResponse \"sniper_mp,0\"")))
        {
            Dvar_RegisterBool("jsg_t5_unavailable_class", false, DVAR_ROM, "Unavailable T5 class");
            d.dvarTest = "jsg_t5_unavailable_class";
            d.enableDvar = "1";
            d.dvarFlags |= 1;
        }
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
        if (s->window.name && !_stricmp(s->window.name, "changeclass") && d.disableColor[3] <= 0)
        {
            const float disabled[] = {0.45f, 0.45f, 0.45f, 1.0f};
            std::copy_n(disabled, 4, d.disableColor);
        }
        d.itemCount = s->itemCount;
        d.items = d.itemCount ? new itemDef_s *[d.itemCount]{} : nullptr;
        for (int i = 0; i < d.itemCount; ++i)
            d.items[i] = Item(s->items[i], &d, d.fontIndex);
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
    if (std::getenv("JSG_T5_MENU_INVENTORY"))
    {
        for (const char *key : {"MP_SPECOPS_NAME", "MP_RUSSIAN_NAME", "MPUI_SPECOPS_SHORT",
                 "MPUI_RUSSIAN_SHORT", "MPUI_CIA", "MPUI_SPETSNAZ"})
        {
            const std::string prefixed = std::string("@") + key;
            const char *value = Text(prefixed.c_str());
            Com_Printf(CON_CHANNEL_UI, "T5 faction localization %s=%s\n", key, value ? value : "");
        }
    }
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
                    if (item && (!strcmp(name, "team_marinesopfor") || !strcmp(name, "changeclass") || !strcmp(name, "changeclass_offline")))
                    {
                        const auto t = textExpressions.find(item);
                        const auto v = visibility.find(item);
                        const auto text = DescribeExpression(t == textExpressions.end() ? nullptr : t->second);
                        const auto visible = DescribeExpression(v == visibility.end() ? nullptr : v->second);
                        if (!text.empty() || !visible.empty())
                            Com_Printf(CON_CHANNEL_UI, "T5 menu expression %s[%d] text={%s} visible={%s}\n", name, i, text.c_str(), visible.c_str());
                    }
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

const char *DB_T5UiLocalize(const char *key)
{
    if (!key || !*key) return "";
    const std::string prefixed = key[0] == '@' ? key : std::string("@") + key;
    const char *value = Text(prefixed.c_str());
    return value && value[0] != '@' ? value : key;
}

Material *DB_T5UiMaterialByName(const char *name)
{
    DBT5AssetView view;
    return name && *name && Resolve(T5::ASSET_TYPE_MATERIAL, name, view)
        ? ConvertMaterial(view.As<T5::Material>()) : nullptr;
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
    ExpressionValue value;
    return EvaluateExpression(*found->second, localClientNum, value) && value.Truth();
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
