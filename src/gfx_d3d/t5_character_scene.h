#pragma once

#include "t5_gameplay_camera.h"

struct IDirect3DDevice9;
constexpr unsigned T5_CHARACTER_CAPACITY=64;
struct T5CharacterFrame
{
    int entity=0, time=0, appearance=1;
    float origin[3]{}, angles[3]{};
    bool crouched=false, airborne=false, aiming=false;
    bool viewWeapon=false;
    float rotation[4]{0,0,0,1}, ads=0;
    int weaponAnim=0, weaponTime=0;
    // Native weapon identity from the equipped snapshot weapon.
    char weaponName[64]{};
};

#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
void R_ClearT5Characters(unsigned client);
void R_QueueT5Character(unsigned client,const T5CharacterFrame &frame);
unsigned R_CopyT5Characters(unsigned client,T5CharacterFrame *frames);
void R_DrawT5Characters(IDirect3DDevice9 *device,const T5WorldCamera &camera,
                        const T5CharacterFrame *frames,unsigned count,unsigned client);
void R_ReleaseT5Characters();
#endif
