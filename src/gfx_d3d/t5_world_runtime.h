#pragma once
#include <d3d9.h>
void R_T5WorldRegisterCommands();
bool R_T5WorldRender(IDirect3DDevice9 *,IDirect3DSwapChain9 *);
void R_T5WorldReleaseForReset();
void R_T5WorldStop();
void R_T5WorldPresentLimitBegin();
void R_T5WorldPresentBegin();
void R_T5WorldPresentEnd(HRESULT result);
