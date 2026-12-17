// cursorreq.h: a pointer target and the order it was asked for, packed into one 64-bit
// word, so the Windows mouse hook and the thread that places the pointer for the custom
// curve can trade it through a single atomic: no lock on the hook's path and no torn
// read of x, y and the sequence number. No OS API, so tests/cursorreq_test.cpp runs anywhere.
#pragma once
#include <cstdint>

namespace smooly {

// x and y keep 20 bits each (-524288..524287 px, far past any virtual screen); seq keeps
// 24 bits and is only ever compared for equality, so wrapping is harmless. seq 0 means
// "nothing asked for yet".
struct CursorReq { uint32_t seq = 0; int x = 0, y = 0; };

inline uint64_t packCursorReq(const CursorReq& r) {
    return ((uint64_t)(r.seq & 0xFFFFFFu) << 40)
         | ((uint64_t)((uint32_t)r.x & 0xFFFFFu) << 20)
         | (uint64_t)((uint32_t)r.y & 0xFFFFFu);
}
inline int signExtend20(uint32_t v) { return (int)v - ((v & 0x80000u) ? 0x100000 : 0); }
inline CursorReq unpackCursorReq(uint64_t p) {
    CursorReq r;
    r.seq = (uint32_t)(p >> 40) & 0xFFFFFFu;
    r.x = signExtend20((uint32_t)(p >> 20) & 0xFFFFFu);
    r.y = signExtend20((uint32_t)p & 0xFFFFFu);
    return r;
}
// The sequence number after `s`, skipping 0.
inline uint32_t nextCursorSeq(uint32_t s) { s = (s + 1) & 0xFFFFFFu; return s ? s : 1; }

} // namespace smooly
