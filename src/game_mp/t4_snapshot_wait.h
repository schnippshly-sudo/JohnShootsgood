#pragma once

// The four slots are the WaW co-op player limit, not the IW3 MP client limit.
struct T4SnapshotWaitSlot
{
    bool captured;
    bool active;
    int outgoing;
    int acknowledged;
};

inline bool T4SnapshotWaitComplete(const T4SnapshotWaitSlot (&slots)[4], int now, int timeout)
{
    if (now >= timeout)
        return true;
    for (const auto &slot : slots)
    {
        // This comparison intentionally reflects the documented WaW binary,
        // including its counterintuitive direction.
        if (slot.captured && slot.active && slot.outgoing < slot.acknowledged)
            return false;
    }
    return true;
}
