#pragma once

#include <cstdint>
#include <string>

struct PathData;
struct pathnode_t;

// A per-level owned copy of an imported graph in the KisakCOD SP layout.
// Valid only between initialization and shutdown, while its script strings live.
bool T4Path_Init(std::string &error);
void T4Path_Shutdown();
PathData *T4Path_Get();
bool IW4Path_GetLinkFlags(const pathnode_t *node, unsigned int linkIndex, uint8_t &flags);
bool IW4Path_GetDangerousNodeTime(const pathnode_t *node, unsigned int teamIndex, int &time);
void IW4Path_MarkDangerousNode(const pathnode_t *node, unsigned int teamIndex, int levelTime);
#if defined(KISAK_UNIFIED_RUNTIME)
bool IW4Path_Init(std::string &error);
#endif
