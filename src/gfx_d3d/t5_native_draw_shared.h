#pragma once

#include <d3d9.h>
#include <vector>

namespace T5 { struct MaterialTechniqueSet; struct MaterialTechnique; struct MaterialPass; }
struct T5NativeImage;

// Provisional native T5 contracts shared by the isolated and world diagnostics.
std::vector<D3DVERTEXELEMENT9> T5BuildWorldDeclaration(const T5::MaterialTechniqueSet &set,
    const T5::MaterialTechnique &tech, const T5::MaterialPass &pass, unsigned &type);
std::vector<D3DVERTEXELEMENT9> T5BuildModelDeclaration(const T5::MaterialPass &pass);
unsigned T5WorldLayerStride(unsigned declarationType);
void T5BindNativeSampler(IDirect3DDevice9 *device, unsigned slot, const T5NativeImage &image, unsigned state);
void T5ApplyWorldState(IDirect3DDevice9 *device, unsigned state0, unsigned state1);
