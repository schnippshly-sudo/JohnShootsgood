#pragma once

struct snd_alias_list_t;
struct WeaponDef;

// The T5 namespace is active only during a native T5 world session.
snd_alias_list_t *SND_T5GetAliasList(const char *name, bool reportMissing = true);
bool SND_T5Active();
void SND_T5BindWeaponAliases(WeaponDef *weapon);
void SND_T5UpdateWeaponNotifies(const WeaponDef *weapon, int weaponAnim, int time, int localClientNum);
void SND_T5ClearAliases();
