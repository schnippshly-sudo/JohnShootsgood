#include <universal/q_shared.h>
#include "fx_system.h"

const dvar_t *fx_mark_profile;
const dvar_t *fx_marks_smodels;
const dvar_t *fx_enable ;
const dvar_t *fx_cull_effect_spawn;
const dvar_t *fx_cull_elem_draw;
const dvar_t *fx_freeze ;
const dvar_t *fx_debugBolt;
const dvar_t *fx_count  ;
const dvar_t *fx_visMinTraceDist;
const dvar_t *fx_drawClouds;
const dvar_t *fx_marks  ;
const dvar_t *fx_draw   ;
const dvar_t *fx_profile;
const dvar_t *fx_cull_elem_spawn;
const dvar_t *fx_marks_ents;
const dvar_t *fx_debugT4FireIsolation;
static const dvar_t *wind_global_vector;
static const dvar_t *wind_global_low_altitude;
static const dvar_t *wind_global_hi_altitude;
static const dvar_t *wind_global_low_strength_percent;

void __cdecl FX_RegisterT4WindDvars(void)
{
    if (wind_global_vector && wind_global_low_altitude && wind_global_hi_altitude && wind_global_low_strength_percent)
        return;

    DvarLimits windAltitude{};
    DvarLimits windStrength{};
    windAltitude.value.min = -100000.0f;
    windAltitude.value.max = 100000.0f;
    windStrength.value.min = -20.0f;
    windStrength.value.max = 20.0f;

    wind_global_vector = Dvar_RegisterVec3(
        "wind_global_vector", 0.0f, 0.0f, 0.0f, -1000.0f, 1000.0f, DVAR_SAVED,
        "World wind velocity in inches per second");
    wind_global_low_altitude = Dvar_RegisterFloat(
        "wind_global_low_altitude", 0.0f, windAltitude, DVAR_SAVED,
        "Altitude where global wind reaches its low-altitude strength");
    wind_global_hi_altitude = Dvar_RegisterFloat(
        "wind_global_hi_altitude", 1.0f, windAltitude, DVAR_SAVED,
        "Altitude where global wind reaches full strength");
    wind_global_low_strength_percent = Dvar_RegisterFloat(
        "wind_global_low_strength_percent", 1.0f, windStrength, DVAR_SAVED,
        "Global wind strength percentage below the low altitude");
}

void __cdecl FX_RegisterDvars(void)
{
    DvarLimits min; // [esp+4h] [ebp-10h]
    DvarLimits mina; // [esp+4h] [ebp-10h]

    // T4 CreateFX scripts set these globals through SetSavedDvar, which only
    // accepts dvars carrying DVAR_SAVED. Wind displacement is applied by the
    // particle update path using the original T4 height interpolation.
    FX_RegisterT4WindDvars();

    fx_enable = Dvar_RegisterBool("fx_enable", true, DVAR_CHEAT, "Toggles all effects processing");
    fx_draw = Dvar_RegisterBool("fx_draw", true, DVAR_CHEAT, "Toggles drawing of effects after processing");
    fx_cull_elem_spawn = Dvar_RegisterBool("fx_cull_elem_spawn", true, DVAR_NOFLAG, "Culls effect elems for spawning");
    fx_cull_elem_draw = Dvar_RegisterBool("fx_cull_elem_draw", true, DVAR_NOFLAG, "Culls effect elems for drawing");
    fx_cull_effect_spawn = Dvar_RegisterBool("fx_cull_effect_spawn", false, DVAR_NOFLAG, "Culls entire effects for spawning");
    fx_marks = Dvar_RegisterBool("fx_marks", true, DVAR_ARCHIVE, "Toggles whether bullet hits leave marks");
    fx_marks_smodels = Dvar_RegisterBool(
        "fx_marks_smodels",
        true,
        DVAR_ARCHIVE,
        "Toggles whether bullet hits leave marks on static models");
	fx_marks_ents = Dvar_RegisterBool("fx_marks_ents", true, DVAR_ARCHIVE, "Toggles whether bullet hits leave marks on entities");
    fx_freeze = Dvar_RegisterBool("fx_freeze", false, DVAR_CHEAT, "Freeze effects");
    min.value.max = 100.0;
    min.value.min = 0.0;
    fx_debugBolt = Dvar_RegisterFloat("fx_debugBolt", 0.0, min, DVAR_CHEAT, "Debug effects bolt");
    fx_count = Dvar_RegisterBool("fx_count", false, DVAR_CHEAT, "Debug effects count");
    mina.value.max = 1000.0;
    mina.value.min = 0.0;
    fx_visMinTraceDist = Dvar_RegisterFloat("fx_visMinTraceDist", 80.0, mina, DVAR_CHEAT, "Minimum visibility trace size");
    fx_profile = Dvar_RegisterInt(
        "fx_profile",
        0,
        (DvarLimits)0x100000000LL,
        DVAR_CHEAT,
        "Turn on FX profiling (specify which local client, with '1' being the first.)");
    fx_mark_profile = Dvar_RegisterInt(
        "fx_mark_profile",
        0,
        (DvarLimits)0x100000000LL,
        DVAR_CHEAT,
        "Turn on FX profiling for marks (specify which local client, with '1' being the first.)");
    fx_drawClouds = Dvar_RegisterBool("fx_drawClouds", true, DVAR_CHEAT, "Toggles the drawing of particle clouds");
    fx_debugT4FireIsolation = Dvar_RegisterInt(
        "fx_debugT4FireIsolation",
        0,
        0,
        12,
        DVAR_NOFLAG,
        "Temporary WaW Nacht diagnostic: modes 1-11 skip or split individual fire layers; 12 keeps only static-fire element 3");
}

void FX_ApplyT4Wind(float influence, float seconds, float position[3])
{
    if (influence == 0.0f || seconds <= 0.0f
        || !wind_global_vector || !wind_global_low_altitude || !wind_global_hi_altitude || !wind_global_low_strength_percent)
        return;

    const float lowAltitude = wind_global_low_altitude->current.value;
    const float highAltitude = wind_global_hi_altitude->current.value;
    float heightFraction = 1.0f;
    if (highAltitude > lowAltitude)
    {
        heightFraction = (position[2] - lowAltitude) / (highAltitude - lowAltitude);
        if (heightFraction < 0.0f) heightFraction = 0.0f;
        else if (heightFraction > 1.0f) heightFraction = 1.0f;
    }
    const float lowWindStrength = wind_global_low_strength_percent->current.value;
    const float windScale = heightFraction + (1.0f - heightFraction) * lowWindStrength;
    const float displacement = seconds * influence * windScale;
    position[0] += wind_global_vector->current.vector[0] * displacement;
    position[1] += wind_global_vector->current.vector[1] * displacement;
    position[2] += wind_global_vector->current.vector[2] * displacement;
}
