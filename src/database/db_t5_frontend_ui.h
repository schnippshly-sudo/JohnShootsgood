#pragma once

struct MenuList;
struct Font_s;
struct menuDef_t;
struct itemDef_s;
struct WeaponDef;
struct Material;

// The returned objects retain the native zones until the UI cache is reset.
MenuList *DB_T5BuildIngameMenus();
void DB_T5ResetUi();
Font_s *DB_T5UiFontForIndex(int index);
bool DB_T5IsUiMenu(const menuDef_t *menu);
bool DB_T5UiItemVisible(int localClientNum, const itemDef_s *item);
const char *DB_T5UiItemText(int localClientNum, itemDef_s *item);
void DB_T5UiUpdateItemMaterial(itemDef_s *item);
const char *DB_T5UiLocalize(const char *key);
Material *DB_T5UiMaterialByName(const char *name);
// Resolve authored T5 HUD materials after the title's UI namespace is ready.
void DB_T5UiApplyWeaponHud(WeaponDef *weapon);
