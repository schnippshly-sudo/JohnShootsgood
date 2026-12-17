#pragma once

#include <cstdint>

struct pathnode_t;

namespace pathnode_pointer_key
{
using key_type = uintptr_t;

static_assert(sizeof(key_type) == sizeof(void *));

inline key_type Encode(const pathnode_t *node)
{
    return reinterpret_cast<key_type>(node);
}

inline const pathnode_t *Decode(key_type key)
{
    return reinterpret_cast<const pathnode_t *>(key);
}
}
