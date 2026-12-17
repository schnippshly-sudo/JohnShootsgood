#pragma once

// Encoded HUD-icon record shared by the console writer and render-thread reader.
// The text stream stores one pointer-width Material handle after three metadata bytes.
// Byte-wise access keeps the deliberately unaligned stream safe on every architecture.
namespace hudicon
{
constexpr int kTypeOffset = 0;
constexpr int kWidthOffset = 1;
constexpr int kHeightOffset = 2;
constexpr int kHandleOffset = 3;
constexpr int kHandleBytes = static_cast<int>(sizeof(void *));
constexpr int kRecordBytes = kHandleOffset + kHandleBytes;

inline void WriteHandle(char *handleField, const void *handle)
{
    const auto *source = reinterpret_cast<const unsigned char *>(&handle);
    for (int i = 0; i < kHandleBytes; ++i)
        handleField[i] = static_cast<char>(source[i]);
}

inline void *ReadHandle(const char *handleField)
{
    void *handle = nullptr;
    auto *destination = reinterpret_cast<unsigned char *>(&handle);
    for (int i = 0; i < kHandleBytes; ++i)
        destination[i] = static_cast<unsigned char>(handleField[i]);
    return handle;
}
}
