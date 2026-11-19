#pragma once

#include <cstdint>

void Com_RemoteLogAppend(const char *message);
void Com_RemoteLogCopy(uint64_t afterSequence, uint32_t lineLimit, char *output, uint32_t outputCapacity,
	uint64_t *nextSequence, bool *truncated);
