// The 1 % and 0.1 % lows of the performance overlay (MKW_PERF_OVERLAY fps): the frame rate of the slowest 1 % and
// 0.1 % of the last 1000 game frames, which players quote in their reports. The idea is MKW-THWOMP's (c35162e4,
// menu.cpp perf_lows; MIT, a fork of this repository). Called on the present thread only while the overlay is on.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void perf_lows_reset(void);
void perf_lows_add(uint64_t frame_ns);   // one game frame's interval
// 1 with both rates written; 0 while fewer than 100 frames are in (a low over a handful says nothing)
int perf_lows_fps(float *low1, float *low01);

#ifdef __cplusplus
}
#endif
