#pragma once

#include <cstdint>
#include <cstring>

namespace gfx::model_surface_stream
{
enum class RecordKind : uint8_t
{
    Hidden,
    Rigid,
    Skinned,
};

struct RecordView
{
    uint8_t *data;
    uint32_t byteCount;
    int32_t tag;
    RecordKind kind;
};

inline bool TryPlanRecord(
    uint32_t totalBytes,
    uint32_t recordBytes,
    uint32_t alignment,
    uint32_t capacity,
    uint32_t *recordOffset,
    uint32_t *newTotalBytes)
{
    if (!recordOffset || !newTotalBytes || alignment == 0
        || (alignment & (alignment - 1)) != 0 || recordBytes < sizeof(int32_t)
        || totalBytes > capacity || (totalBytes & (alignment - 1)) != 0)
        return false;

    const uint32_t padding = (alignment - (recordBytes & (alignment - 1))) & (alignment - 1);
    if (recordBytes > UINT32_MAX - padding)
        return false;
    const uint32_t alignedBytes = recordBytes + padding;
    if (alignedBytes > capacity - totalBytes)
        return false;

    *recordOffset = totalBytes;
    *newTotalBytes = totalBytes + alignedBytes;
    return true;
}

// Atomically reserves a native-aligned byte range from the shared renderer
// arena.  The padding is included in the published cursor so concurrent
// surface producers cannot return overlapping records.
inline bool TryReserveAligned(
    volatile long *counter,
    uint32_t byteCount,
    uint32_t capacity,
    uint32_t alignment,
    uint32_t *offset)
{
    if (!counter || !offset || !byteCount || alignment == 0
        || (alignment & (alignment - 1)) != 0)
        return false;

    long observed = InterlockedCompareExchange(counter, 0, 0);
    for (;;)
    {
        if (observed < 0 || static_cast<uint32_t>(observed) > capacity)
            return false;

        const uint32_t current = static_cast<uint32_t>(observed);
        const uint32_t padding = (alignment - (current & (alignment - 1))) & (alignment - 1);
        if (current > UINT32_MAX - padding)
            return false;
        const uint32_t alignedOffset = current + padding;
        if (alignedOffset > capacity || byteCount > capacity - alignedOffset)
            return false;
        const uint32_t end = alignedOffset + byteCount;

        const long previous = InterlockedCompareExchange(
            counter, static_cast<long>(end), observed);
        if (previous == observed)
        {
            *offset = alignedOffset;
            return true;
        }
        observed = previous;
    }
}

class Cursor
{
public:
    Cursor(void *data, uint32_t byteCount, uint32_t recordCount)
        : begin_(static_cast<uint8_t *>(data)), byteCount_(byteCount), recordCount_(recordCount),
          valid_(data != nullptr && (byteCount & 3) == 0)
    {
    }

    bool Next(
        uint32_t alignment,
        uint32_t hiddenBytes,
        uint32_t skinnedBytes,
        uint32_t rigidBytes,
        RecordView *view)
    {
        if (!view || !valid_ || recordIndex_ >= recordCount_
            || alignment < sizeof(int32_t) || (alignment & (alignment - 1)) != 0
            || offset_ > byteCount_ || byteCount_ - offset_ < sizeof(int32_t))
            return Fail();

        const uintptr_t address = reinterpret_cast<uintptr_t>(begin_ + offset_);
        if ((address & (alignment - 1)) != 0)
            return Fail();

        int32_t tag = 0;
        std::memcpy(&tag, begin_ + offset_, sizeof(tag));
        RecordKind kind = RecordKind::Skinned;
        uint32_t recordBytes = skinnedBytes;
        if (tag == -3)
        {
            kind = RecordKind::Hidden;
            recordBytes = hiddenBytes;
        }
        else if (tag == -2)
        {
            kind = RecordKind::Rigid;
            recordBytes = rigidBytes;
        }
        else if (tag < -1)
        {
            return Fail();
        }

        if (recordBytes < sizeof(int32_t) || (recordBytes & (alignment - 1)) != 0
            || recordBytes > byteCount_ - offset_)
            return Fail();

        view->data = begin_ + offset_;
        view->byteCount = recordBytes;
        view->tag = tag;
        view->kind = kind;
        offset_ += recordBytes;
        ++recordIndex_;
        return true;
    }

    bool Finished() const
    {
        return valid_ && recordIndex_ == recordCount_ && offset_ == byteCount_;
    }

private:
    bool Fail()
    {
        valid_ = false;
        return false;
    }

    uint8_t *begin_;
    uint32_t byteCount_;
    uint32_t recordCount_;
    uint32_t offset_ = 0;
    uint32_t recordIndex_ = 0;
    bool valid_;
};
} // namespace gfx::model_surface_stream
