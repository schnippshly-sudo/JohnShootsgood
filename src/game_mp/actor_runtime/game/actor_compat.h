#pragma once

#include <universal/assertive.h>
#include <universal/profile.h>

// The retail actor decompilation used a boolean assertion helper whose false
// result selected an explicit debug break. This tree exposes the equivalent
// assertion reporting entry point as void; preserve the report and let the
// original call-site debug break run afterward.
#ifndef Assert_MyHandler
#define Assert_MyHandler(...) (MyAssertHandler(__VA_ARGS__), false)
#endif
