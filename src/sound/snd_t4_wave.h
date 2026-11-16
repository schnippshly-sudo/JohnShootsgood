#pragma once
#include <cstdint>
#include <string>
#include <vector>

bool SND_DecodeT4Adpcm(const void *buffer, uint32_t size, std::vector<uint8_t> &pcm,
    uint32_t &sampleRate, uint32_t &channels, std::string &error);
