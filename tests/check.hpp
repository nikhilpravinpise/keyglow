// A test is a condition and what it means.
#pragma once
#include <cstdio>

inline int failures = 0;
#define CHECK(condition, what)              \
    do {                                    \
        if (!(condition)) {                 \
            ++failures;                     \
            std::printf("FAIL %s\n", what); \
        }                                   \
    } while (0)
