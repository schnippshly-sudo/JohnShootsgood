#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Decode original T4 xWMA bytes to 16-bit PCM using the Windows WMA decoder.
bool SND_DecodeT4Xwma(const void *data, uint32_t size, std::vector<uint8_t> &pcm,
                      uint32_t &sampleRate, uint32_t &channels, std::string &error);
