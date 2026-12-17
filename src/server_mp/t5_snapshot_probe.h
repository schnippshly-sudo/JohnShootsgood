#pragma once

#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
// Accessed on the local server thread by the frame and snapshot paths.
namespace T5SnapshotProbe
{
    inline int entity=-1, removed=-1, stage=-1, serial=0;
}
#endif
