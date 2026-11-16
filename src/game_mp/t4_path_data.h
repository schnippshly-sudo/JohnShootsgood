#pragma once

#include <string>

struct PathData;

// A per-level owned copy of the retained WaW graph in the KisakCOD SP layout.
// Valid only between initialization and shutdown, while its script strings live.
bool T4Path_Init(std::string &error);
void T4Path_Shutdown();
PathData *T4Path_Get();
