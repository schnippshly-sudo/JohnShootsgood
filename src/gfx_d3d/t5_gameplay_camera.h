#pragma once
#include <cmath>

struct T5WorldCamera
{
    float position[3]{};
    float yaw = 0, pitch = 0, fov = 75, nearClip = 1, viewModelNearClip = 0.1f, farClip = 16000, speed = 300;
    bool nativeFov = false;
    bool gameplayView = false;
    float viewAxis[3][3]{};
    float tanHalfFovX=0, tanHalfFovY=0;
};
// Copy the finalized gameplay refdef by value before crossing a render-thread
// boundary. The caller remains responsible for submitting it with its frame.
template<class Refdef>
bool T5GameplayCameraFromRefdef(const Refdef &ref,float resolvedNear,T5WorldCamera &out)
{
    if(!ref.width || !ref.height || !std::isfinite(ref.tanHalfFovX) ||
       !std::isfinite(ref.tanHalfFovY) || ref.tanHalfFovX<=0 || ref.tanHalfFovY<=0 ||
       !std::isfinite(resolvedNear) || resolvedNear<=0) return false;
    T5WorldCamera camera;
    for(int i=0;i<3;++i)
    {
        if(!std::isfinite(ref.vieworg[i])) return false;
        camera.position[i]=ref.vieworg[i];
        for(int j=0;j<3;++j)
        {
            if(!std::isfinite(ref.viewaxis[i][j])) return false;
            camera.viewAxis[i][j]=ref.viewaxis[i][j];
        }
    }
    // Reject incomplete or degenerate view bases.
    for(int i=0;i<3;++i) for(int j=0;j<3;++j)
    {
        float dot=0;
        for(int k=0;k<3;++k) dot+=camera.viewAxis[i][k]*camera.viewAxis[j][k];
        if(std::abs(dot-(i==j?1.f:0.f))>0.01f) return false;
    }
    camera.nearClip=resolvedNear;
    camera.tanHalfFovX=ref.tanHalfFovX; camera.tanHalfFovY=ref.tanHalfFovY;
    camera.gameplayView=true; out=camera; return true;
}
