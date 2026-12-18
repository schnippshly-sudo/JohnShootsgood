#pragma once

// Snapshot character identities. Zero retains the IW3 character path.
enum JsgT5Appearance
{
    JSG_T5_APPEARANCE_CIA=1,
    JSG_T5_APPEARANCE_SPETSNAZ=2
};

inline bool JSG_IsT5Appearance(int value)
{
    return value==JSG_T5_APPEARANCE_CIA || value==JSG_T5_APPEARANCE_SPETSNAZ;
}
