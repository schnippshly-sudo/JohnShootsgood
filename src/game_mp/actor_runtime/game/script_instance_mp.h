#pragma once
#include <cstdint>

enum scriptInstance_t : int32_t
{
    SCRIPTINSTANCE_SERVER = 0,
    SCRIPTINSTANCE_CLIENT = 1,
    SCRIPT_INSTANCE_MAX = 2,
};