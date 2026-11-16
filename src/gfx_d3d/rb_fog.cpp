#include <universal/q_shared.h>
#include "rb_fog.h"
#include "r_dvars.h"
#include "r_utils.h"
#include "r_state.h"
#include "r_fog.h"
#include <cmath>


void __cdecl R_SetFrameFog(GfxCmdBufInput *input)
{
    float fogColorVec[4]; // [esp+1Ch] [ebp-28h] BYREF
    const GfxBackEndData *data; // [esp+2Ch] [ebp-18h]
    float parms[4]; // [esp+30h] [ebp-14h] BYREF
    const GfxFog *fog; // [esp+40h] [ebp-4h]

    if (r_fog->current.enabled)
    {
        data = input->data;
        iassert( data );
        fog = &data->fogSettings;
        Byte4UnpackBgra((const uint8_t *)&data->fogSettings.color, fogColorVec);
        R_SetInputCodeConstantFromVec4(input, CONST_SRC_CODE_FOG_COLOR, fogColorVec);
        parms[0] = 0.0;
        parms[1] = 1.0;
        parms[2] = -fog->density;
        parms[3] = fog->fogStart * fog->density;
        R_SetInputCodeConstantFromVec4(input, CONST_SRC_CODE_FOG, parms);
    }
    else
    {
        R_SetInputCodeConstant(input, CONST_SRC_CODE_FOG, 0.0, 1.0, 0.0, 0.0);
    }
}

void __cdecl R_SetT4FrameFog(GfxCmdBufInput *input, float viewHeight)
{
    float fog[9]{};
    if (!input || !r_fog->current.enabled || !R_GetT4VolumetricFog(fog))
        return;

    // WaW/BO1's native fog shader uses two exponential height-fog vectors.
    // Preserve the retail SetVolFog values and derive those vectors per view.
    constexpr float ln2 = 0.6931471805599453f;
    const float density = fog[1];
    const float maxDensity = 100.0f * density;
    const float viewerHeight = viewHeight - fog[3];
    const float exponent = std::log(density / maxDensity) - fog[2] * viewerHeight * ln2;
    float fogParms[4] = { exponent, -maxDensity, density * fog[0], -fog[2] * ln2 };
    if (fog[2] > 0.0f)
        fogParms[1] *= ln2;
    const float fogColor[4] = { fog[4], fog[5], fog[6], fog[7] };
    R_SetInputCodeConstantFromVec4(input, CONST_SRC_CODE_FOG, fogParms);
    R_SetInputCodeConstantFromVec4(input, CONST_SRC_CODE_FOG_COLOR, fogColor);
}
