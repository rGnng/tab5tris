// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include "xoshiro128plusplus.h"
using u8 = uint8_t;
using s8 = int8_t;
using u16 = uint16_t;
using u32 = uint32_t;
#define ALIGN(n) __attribute__((aligned(n)))
inline auto randNext() { return nextXoshiro(); }
inline auto randNext2() { return nextXoshiro2(); }
inline void randSetFullState2(u32 seed) { setXoshiroState2(seed); }
inline void memset32_fast(void* p, int v, size_t n) { std::fill_n(static_cast<int*>(p), n, v); }
inline void memset16(void* p, u16 v, size_t n) { std::fill_n(static_cast<u16*>(p), n, v); }
inline void memcpy32_fast(void* p, const void* q, size_t n) { memcpy(p,q,n*4); }
inline void memcpy16_fast(void* p, const void* q, size_t n) { memcpy(p,q,n*2); }
#define INLINE inline
constexpr int REPLAY_MAX_MOVES = 8192;
constexpr int REPLAY_BUF_SIZE = 16384;
constexpr int CASCADE_DELAY = 4;
constexpr int CASCADE_INSTANT = 0;
constexpr bool proMode = false;
using std::min;
using std::max;
inline int countBits(u16 x) { return __builtin_popcount(x); }
#define memcpy32 memcpy32_fast
#define memset32 memset32_fast
