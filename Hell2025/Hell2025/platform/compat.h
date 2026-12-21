// Force-included into every file on macOS and Linux: what MSVC provides without an #include
#pragma once

#ifdef __cplusplus
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#else
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#endif

#ifndef _WIN32
#define __debugbreak() __builtin_trap()
#endif
