#pragma once

// A frame-local copy of a snapshot's inline brush transform.
struct T5DynamicBrush
{
    unsigned entity=0,model=0;
    float origin[3]{},axis[3][3]{};
};
